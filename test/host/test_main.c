// The boot order, and when new firmware is kept or rolled back
#include "fakes.h"
#include <string.h>

void app_main(void);

static char calls[200];
static esp_ota_img_states_t image;
static esp_err_t server_result;
static int online_after_sec; // -1 for never

static void note(const char *name) {
    strcat(strcat(calls, name), " ");
}

void relay_init(void) { note("relays"); }
void relay_stop_all(void) { note("stop"); }
esp_err_t nvs_flash_init(void) { note("nvs"); return ESP_OK; }
void wifi_init_sta(void) { note("wifi"); }
bool wifi_is_connected(void) {
    return online_after_sec >= 0 && xTaskGetTickCount() >= pdMS_TO_TICKS(online_after_sec * 1000);
}
esp_err_t init_spiffs(void) { note("spiffs"); return ESP_OK; }
esp_err_t routine_store_init(void) { note("routines"); return ESP_OK; }
esp_err_t web_server_start(void) { note("server"); return server_result; }

const esp_partition_t *esp_ota_get_running_partition(void) { return NULL; }
esp_err_t esp_ota_get_state_partition(const esp_partition_t *partition, esp_ota_img_states_t *state) {
    (void)partition;
    *state = image;
    return ESP_OK;
}
esp_err_t esp_ota_mark_app_valid_cancel_rollback(void) { note("keep"); return ESP_OK; }
esp_err_t esp_ota_mark_app_invalid_rollback_and_reboot(void) { note("rollback"); return ESP_FAIL; }

static uint32_t boot(esp_ota_img_states_t state, esp_err_t server, int online) {
    fake_reset(0);
    calls[0] = '\0';
    image = state;
    server_result = server;
    online_after_sec = online;
    app_main();
    return xTaskGetTickCount() / configTICK_RATE_HZ;
}

#define BOOT "relays nvs wifi spiffs routines server "

static void valves_are_shut_first(void) {
    boot(ESP_OTA_IMG_VALID, ESP_OK, 0);
    CHECK(strncmp(calls, "relays ", 7) == 0);
}

static void proven_firmware_is_left_alone(void) {
    CHECK(boot(ESP_OTA_IMG_VALID, ESP_FAIL, -1) == 0);
    CHECK(strcmp(calls, BOOT) == 0);
}

static void new_firmware_is_kept_once_online(void) {
    CHECK(boot(ESP_OTA_IMG_PENDING_VERIFY, ESP_OK, 20) == 20);
    CHECK(strcmp(calls, BOOT "keep ") == 0);
}

static void new_firmware_that_stays_offline_is_rolled_back(void) {
    CHECK(boot(ESP_OTA_IMG_PENDING_VERIFY, ESP_OK, -1) == 300);
    CHECK(strcmp(calls, BOOT "stop rollback ") == 0);
}

static void new_firmware_without_a_server_is_rolled_back_at_once(void) {
    CHECK(boot(ESP_OTA_IMG_PENDING_VERIFY, ESP_FAIL, 0) == 0);
    CHECK(strcmp(calls, BOOT "stop rollback ") == 0);
}

int main(void) {
    RUN(valves_are_shut_first);
    RUN(proven_firmware_is_left_alone);
    RUN(new_firmware_is_kept_once_online);
    RUN(new_firmware_that_stays_offline_is_rolled_back);
    RUN(new_firmware_without_a_server_is_rolled_back_at_once);
    return tests_failed != 0;
}
