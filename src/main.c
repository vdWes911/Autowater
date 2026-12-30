#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "relay_controller.h"
#include "routine_store.h"
#include "web_server.h"
#include "wifi_manager.h"
#include "nvs_flash.h"
#include "esp_ota_ops.h"

#ifndef CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE
#error "Rollback is off. Delete sdkconfig.<board> so that it is rebuilt from sdkconfig.defaults."
#endif

#define WIFI_WAIT_SEC 300 // How long new firmware gets to come online

static const char *TAG = "APP";

// New firmware is on trial until it can be reached over Wi-Fi, because that is what
// it takes to upload a fix. If it can't, or it restarts before then, the previous
// firmware comes back.
static void confirm_new_firmware(bool server_started) {
    esp_ota_img_states_t state;
    if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) != ESP_OK ||
        state != ESP_OTA_IMG_PENDING_VERIFY) return;

    for (int i = 0; server_started && i < WIFI_WAIT_SEC && !wifi_is_connected(); i++) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
    if (server_started && wifi_is_connected()) {
        esp_err_t err = esp_ota_mark_app_valid_cancel_rollback();
        if (err == ESP_OK) ESP_LOGI(TAG, "New firmware works, keeping it");
        else ESP_LOGE(TAG, "Couldn't confirm the new firmware (%s)", esp_err_to_name(err));
        return;
    }

    ESP_LOGE(TAG, "New firmware didn't come online, going back to the previous one");
    relay_stop_all();
    esp_err_t err = esp_ota_mark_app_invalid_rollback_and_reboot(); // Only returns if it fails
    ESP_LOGE(TAG, "Couldn't go back (%s)", esp_err_to_name(err));
}

void app_main(void) {
    // First, so the valves are shut whatever happens to the rest
    relay_init();

    // Initialize NVS (needed for Wi-Fi)
    esp_err_t err = nvs_flash_init();
    if (err != ESP_OK) ESP_LOGE(TAG, "Failed to initialize NVS (%s)", esp_err_to_name(err));

    // Initialize Wi-Fi
    wifi_init_sta();

    // Initialize SPIFFS for web files
    if (init_spiffs() != ESP_OK) {
        ESP_LOGE(TAG, "Failed to initialize SPIFFS");
    }

    // Load routines from NVS, copying them over from SPIFFS the first time
    routine_store_init();

    confirm_new_firmware(web_server_start() == ESP_OK);
}
