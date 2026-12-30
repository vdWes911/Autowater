#pragma once
#include "esp_err.h"
#include "cJSON.h"

// Routines live in NVS, which neither firmware nor filesystem updates touch.

// Copies routines from the old /spiffs/routines.json the first time round.
// Call after NVS and SPIFFS are up. An error means usable routines are still only
// in that file.
esp_err_t routine_store_init(void);

// Returns a JSON array of {name, steps: [{id, duration}]}, duration in minutes.
// Never NULL unless out of memory. The caller frees it with cJSON_Delete.
cJSON *routine_store_load(void);

// Checks and saves. ESP_ERR_INVALID_ARG: not valid routines.
// ESP_ERR_INVALID_SIZE: too much to store. On any error the old routines stay.
esp_err_t routine_store_save(const char *json);
