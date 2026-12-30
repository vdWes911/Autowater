#include "routine_store.h"
#include "relay_controller.h"
#include "esp_log.h"
#include "nvs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STORE_NAMESPACE "autowater"
#define STORE_KEY "routines"
#define OLD_FILE "/spiffs/routines.json"
// NVS writes the new copy before dropping the old one, so leave it room in 16 KB
#define MAX_STORED 3072
#define MAX_OLD_FILE 8192

static const char *TAG = "STORE";

// Keeps only the fields we use. The old files also carry station names, order and
// an enabled flag. Returns NULL if the input isn't a list of valid routines.
static cJSON *normalise(const char *json) {
    cJSON *in = cJSON_Parse(json);
    cJSON *out = cJSON_CreateArray();
    bool ok = cJSON_IsArray(in) && out;

    cJSON *routine;
    if (ok) cJSON_ArrayForEach(routine, in) {
        cJSON *name = cJSON_GetObjectItem(routine, "name");
        cJSON *steps = cJSON_GetObjectItem(routine, "steps");
        if (!cJSON_IsString(name) || !cJSON_IsArray(steps)) {
            ok = false;
            break;
        }
        cJSON *copy = cJSON_CreateObject();
        cJSON_AddItemToArray(out, copy);
        cJSON_AddStringToObject(copy, "name", name->valuestring);
        cJSON *copy_steps = cJSON_AddArrayToObject(copy, "steps");

        cJSON *step;
        cJSON_ArrayForEach(step, steps) {
            if (cJSON_IsFalse(cJSON_GetObjectItem(step, "enabled"))) continue;
            cJSON *id = cJSON_GetObjectItem(step, "id");
            cJSON *duration = cJSON_GetObjectItem(step, "duration");
            if (!cJSON_IsNumber(id) || id->valueint < 0 || id->valueint >= NUM_RELAYS ||
                !cJSON_IsNumber(duration) || duration->valueint < 1 ||
                duration->valueint > MAX_ON_TIME_SEC / 60 ||
                cJSON_GetArraySize(copy_steps) >= MAX_ROUTINE_STEPS) {
                ok = false;
                break;
            }
            cJSON *copy_step = cJSON_CreateObject();
            cJSON_AddItemToArray(copy_steps, copy_step);
            cJSON_AddNumberToObject(copy_step, "id", id->valueint);
            cJSON_AddNumberToObject(copy_step, "duration", duration->valueint);
        }
        if (!ok) break;
    }

    cJSON_Delete(in);
    if (ok) return out;
    cJSON_Delete(out);
    return NULL;
}

esp_err_t routine_store_save(const char *json) {
    cJSON *routines = normalise(json);
    if (!routines) return ESP_ERR_INVALID_ARG;
    char *text = cJSON_PrintUnformatted(routines);
    cJSON_Delete(routines);
    if (!text) return ESP_ERR_NO_MEM;

    size_t size = strlen(text) + 1;
    nvs_handle_t nvs;
    esp_err_t err = size > MAX_STORED ? ESP_ERR_INVALID_SIZE : nvs_open(STORE_NAMESPACE, NVS_READWRITE, &nvs);
    if (err == ESP_OK) {
        err = nvs_set_blob(nvs, STORE_KEY, text, size);
        if (err == ESP_OK) err = nvs_commit(nvs);
        nvs_close(nvs);
    }
    free(text);
    if (err != ESP_OK) ESP_LOGE(TAG, "Saving routines failed (%s)", esp_err_to_name(err));
    return err;
}

static char *read_stored(void) {
    nvs_handle_t nvs;
    if (nvs_open(STORE_NAMESPACE, NVS_READONLY, &nvs) != ESP_OK) return NULL;
    size_t size = 0;
    char *text = NULL;
    if (nvs_get_blob(nvs, STORE_KEY, NULL, &size) == ESP_OK && size > 0 && (text = malloc(size + 1))) {
        if (nvs_get_blob(nvs, STORE_KEY, text, &size) == ESP_OK) {
            text[size] = '\0';
        } else {
            free(text);
            text = NULL;
        }
    }
    nvs_close(nvs);
    return text;
}

cJSON *routine_store_load(void) {
    char *text = read_stored();
    cJSON *routines = text ? cJSON_Parse(text) : NULL;
    free(text);
    return routines ? routines : cJSON_CreateArray();
}

esp_err_t routine_store_init(void) {
    char *stored = read_stored();
    if (stored) {
        free(stored);
        return ESP_OK;
    }
    FILE *f = fopen(OLD_FILE, "r");
    if (!f) return ESP_OK;
    esp_err_t err = ESP_ERR_NO_MEM;
    char *text = calloc(1, MAX_OLD_FILE + 1);
    if (text) {
        fread(text, 1, MAX_OLD_FILE, f);
        // The file stays where it is, so going back to the old firmware still works
        err = routine_store_save(text);
        if (err == ESP_OK) ESP_LOGI(TAG, "Copied routines from " OLD_FILE);
    }
    free(text);
    fclose(f);
    return err == ESP_ERR_INVALID_ARG ? ESP_OK : err; // Nothing usable in there
}
