#include "web_server.h"
#include "auth.h"
#include "recovery_page.h"
#include "relay_controller.h"
#include "routine_store.h"
#include "cJSON.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_spiffs.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define MAX_BODY 4096

// cJSON parses nested lists recursively, and anyone on the network can post to
// /api/login. Its default limit of 1000 levels would overflow the server's stack.
// Set in the top CMakeLists.txt.
_Static_assert(CJSON_NESTING_LIMIT <= 10, "CJSON_NESTING_LIMIT is too high for the web server's stack");

static const char *TAG = "WEB";

esp_err_t init_spiffs(void) {
    esp_vfs_spiffs_conf_t conf = {
        .base_path = "/spiffs",
        .partition_label = NULL,
        .max_files = 5,
        // A half-finished upload won't mount. The recovery page takes over then,
        // and formatting would only delay it.
        .format_if_mount_failed = false
    };
    esp_err_t err = esp_vfs_spiffs_register(&conf);
    if (err != ESP_OK) ESP_LOGE(TAG, "Failed to mount SPIFFS (%s)", esp_err_to_name(err));
    return err;
}

// --- Helpers ---

static esp_err_t send_error(httpd_req_t *req, const char *status, const char *message) {
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_sendstr(req, message);
}

// Closes the connection too, which throws away any body we haven't read
static esp_err_t fail(httpd_req_t *req, const char *status, const char *message) {
    httpd_resp_set_hdr(req, "Connection", "close");
    send_error(req, status, message);
    return ESP_FAIL;
}

static esp_err_t send_json(httpd_req_t *req, cJSON *json) {
    char *text = cJSON_PrintUnformatted(json);
    cJSON_Delete(json);
    if (!text) return fail(req, "500 Internal Server Error", "Out of memory");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t err = httpd_resp_sendstr(req, text);
    free(text);
    return err;
}

// Other websites can't send this header, so they can't post on your behalf
static bool from_our_page(httpd_req_t *req) {
    return httpd_req_get_hdr_value_len(req, "X-Autowater") > 0;
}

static bool query_value(httpd_req_t *req, const char *key, char *out, size_t size) {
    char query[96];
    return httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK &&
           httpd_query_key_value(query, key, out, size) == ESP_OK;
}

static char *read_body(httpd_req_t *req) {
    if (req->content_len == 0 || req->content_len > MAX_BODY) return NULL;
    char *body = malloc(req->content_len + 1);
    size_t received = 0;
    int timeouts = 0;
    while (body && received < req->content_len) {
        int ret = httpd_req_recv(req, body + received, req->content_len - received);
        if (ret == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 3) continue;
        if (ret <= 0) {
            free(body);
            return NULL;
        }
        received += ret;
    }
    if (body) body[received] = '\0';
    return body;
}

// --- Relays and routines ---

static const char *mode_to_str(relay_mode_t mode) {
    return mode == RELAY_MODE_MANUAL ? "manual" : mode == RELAY_MODE_TIMED ? "timed" : "off";
}

static cJSON *steps_to_json(const run_step_t *steps, int count) {
    cJSON *list = cJSON_CreateArray();
    for (int i = 0; i < count; i++) {
        cJSON *step = cJSON_CreateObject();
        cJSON_AddNumberToObject(step, "id", steps[i].relay_id);
        cJSON_AddNumberToObject(step, "sec", steps[i].duration_sec);
        cJSON_AddItemToArray(list, step);
    }
    return list;
}

static esp_err_t send_status(httpd_req_t *req) {
    cJSON *root = cJSON_CreateObject();
    cJSON *relays = cJSON_AddArrayToObject(root, "relays");
    for (int i = 0; i < NUM_RELAYS; i++) {
        relay_mode_t mode = relay_get_mode(i);
        cJSON *relay = cJSON_CreateObject();
        cJSON_AddNumberToObject(relay, "id", i);
        cJSON_AddStringToObject(relay, "state", mode != RELAY_MODE_OFF ? "on" : "off");
        cJSON_AddStringToObject(relay, "mode", mode_to_str(mode));
        cJSON_AddNumberToObject(relay, "rem", relay_get_remaining_time(i));
        cJSON_AddItemToArray(relays, relay);
    }

    run_status_t run;
    relay_get_run_status(&run);
    if (run.kind != RUN_NONE) {
        cJSON *json = cJSON_AddObjectToObject(root, "run");
        cJSON_AddStringToObject(json, "kind", run.kind == RUN_ROUTINE ? "routine" : "queue");
        if (run.kind == RUN_ROUTINE) {
            cJSON_AddStringToObject(json, "name", run.name);
            cJSON_AddNumberToObject(json, "index", run.routine_index);
        }
        cJSON_AddNumberToObject(json, "step", run.current_step);
        cJSON_AddNumberToObject(json, "rem", run.step_remaining_sec);
        cJSON_AddItemToObject(json, "steps", steps_to_json(run.steps, run.num_steps));
        cJSON_AddItemToObject(json, "pending", steps_to_json(run.pending, run.num_pending));
    }
    return send_json(req, root);
}

static esp_err_t status_handler(httpd_req_t *req) {
    return send_status(req);
}

// /api/relay?id=0&action=on|off|toggle|timed&duration=<seconds>
static esp_err_t relay_handler(httpd_req_t *req) {
    char id[8], action[8], duration[12];
    if (!query_value(req, "id", id, sizeof(id)) || !query_value(req, "action", action, sizeof(action))) {
        return fail(req, HTTPD_400, "Missing id or action");
    }
    char *end;
    long relay = strtol(id, &end, 10);
    if (end == id || *end || relay < 0 || relay >= NUM_RELAYS) return fail(req, HTTPD_400, "Invalid relay ID");

    if (strcmp(action, "toggle") == 0) {
        strcpy(action, relay_get_mode(relay) == RELAY_MODE_OFF ? "on" : "off");
    }
    if (strcmp(action, "on") == 0) {
        relay_switch_on(relay);
    } else if (strcmp(action, "off") == 0) {
        relay_switch_off(relay);
    } else if (strcmp(action, "timed") == 0) {
        long seconds = query_value(req, "duration", duration, sizeof(duration)) ? strtol(duration, NULL, 10) : 0;
        if (seconds <= 0) return fail(req, HTTPD_400, "Invalid duration");
        relay_queue_timer(relay, seconds);
    } else {
        return fail(req, HTTPD_400, "Invalid action");
    }
    return send_status(req);
}

// /api/routine/control?action=start&index=0, or action=skip|stop.
// Skip and stop work on the timer queue too.
static esp_err_t run_handler(httpd_req_t *req) {
    char action[8], index[8];
    if (!query_value(req, "action", action, sizeof(action))) return fail(req, HTTPD_400, "Missing action");

    if (strcmp(action, "stop") == 0) {
        relay_stop_all();
    } else if (strcmp(action, "skip") == 0) {
        relay_skip_step();
    } else if (strcmp(action, "start") == 0) {
        if (!query_value(req, "index", index, sizeof(index))) return fail(req, HTTPD_400, "Missing routine index");
        cJSON *routines = routine_store_load();
        cJSON *routine = cJSON_GetArrayItem(routines, atoi(index));
        cJSON *name = cJSON_GetObjectItem(routine, "name");
        run_step_t steps[MAX_ROUTINE_STEPS];
        int count = 0;
        cJSON *step;
        // The store only accepts valid steps, and no more than MAX_ROUTINE_STEPS
        cJSON_ArrayForEach(step, cJSON_GetObjectItem(routine, "steps")) {
            if (count == MAX_ROUTINE_STEPS) break;
            steps[count].relay_id = cJSON_GetObjectItem(step, "id")->valueint;
            steps[count++].duration_sec = cJSON_GetObjectItem(step, "duration")->valueint * 60;
        }
        const char *problem = !cJSON_IsString(name) ? "That routine no longer exists"
            : count == 0 ? "That routine has no steps"
            : !relay_start_routine(name->valuestring, atoi(index), steps, count) ? "Something is already running"
            : NULL;
        cJSON_Delete(routines);
        if (problem) return fail(req, "409 Conflict", problem);
    } else {
        return fail(req, HTTPD_400, "Invalid action");
    }
    return send_status(req);
}

static esp_err_t routines_get_handler(httpd_req_t *req) {
    return send_json(req, routine_store_load());
}

static esp_err_t routines_save_handler(httpd_req_t *req) {
    char *body = read_body(req);
    if (!body) return fail(req, HTTPD_400, "The routines are missing or too large");
    esp_err_t err = routine_store_save(body);
    free(body);
    if (err == ESP_ERR_INVALID_ARG) return fail(req, HTTPD_400, "Those routines aren't valid");
    if (err == ESP_ERR_INVALID_SIZE) return fail(req, HTTPD_400, "Too many routines to store. Delete one first.");
    if (err != ESP_OK) return fail(req, HTTPD_500, "The controller couldn't save the routines");
    return send_json(req, routine_store_load());
}

// --- Sign-in ---

static esp_err_t login_handler(httpd_req_t *req) {
    char *body = read_body(req);
    cJSON *json = body ? cJSON_Parse(body) : NULL;
    cJSON *password = cJSON_GetObjectItem(json, "password");
    char cookie[160];
    auth_result_t result = cJSON_IsString(password)
        ? auth_sign_in(password->valuestring, cJSON_IsTrue(cJSON_GetObjectItem(json, "remember")), cookie, sizeof(cookie))
        : AUTH_WRONG_PASSWORD;
    cJSON_Delete(json);
    free(body);

    switch (result) {
        case AUTH_OK:
            httpd_resp_set_hdr(req, "Set-Cookie", cookie);
            return httpd_resp_sendstr(req, "Signed in");
        case AUTH_WRONG_PASSWORD: return fail(req, "403 Forbidden", "That password isn't right");
        case AUTH_TOO_SHORT: return fail(req, HTTPD_400, "Use at least 8 characters");
        case AUTH_TOO_MANY_TRIES: return fail(req, "429 Too Many Requests", "Too many tries. Wait 30 seconds.");
        default: return fail(req, HTTPD_500, "The controller couldn't sign you in");
    }
}

static esp_err_t logout_handler(httpd_req_t *req) {
    char all[4];
    if (auth_sign_out(req, query_value(req, "all", all, sizeof(all))) != ESP_OK) {
        return fail(req, HTTPD_500, "The controller couldn't sign you out");
    }
    httpd_resp_set_hdr(req, "Set-Cookie", "session=; Path=/; HttpOnly; SameSite=Strict; Max-Age=0");
    return httpd_resp_sendstr(req, "Signed out");
}

// --- Updates ---

// /api/ota?type=app|spiffs
static esp_err_t ota_handler(httpd_req_t *req) {
    char type[8] = "";
    query_value(req, "type", type, sizeof(type));
    bool is_spiffs = strcmp(type, "spiffs") == 0;
    if (!is_spiffs && strcmp(type, "app") != 0) return fail(req, HTTPD_400, "Invalid update type");

    const esp_partition_t *partition = is_spiffs
        ? esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS, "storage")
        : esp_ota_get_next_update_partition(NULL);
    if (!partition) return fail(req, HTTPD_500, "Update partition not found");
    // Filesystem images always fill the partition, so this also catches the wrong file
    if (is_spiffs ? req->content_len != partition->size : req->content_len > partition->size) {
        // Keep the connection open, or the browser never gets to see why
        return send_error(req, HTTPD_400, is_spiffs ? "That isn't a web pages file for this controller" : "That firmware is too large");
    }

    // Last chance to rescue routines that are still in the old file
    if (is_spiffs && routine_store_init() != ESP_OK) {
        return send_error(req, HTTPD_500, "Stopped, because your routines couldn't be copied to safety first");
    }

    char *buf = malloc(4096);
    if (!buf) return fail(req, HTTPD_500, "Out of memory");

    // Erasing and writing flash holds everything up, so don't leave water running
    relay_stop_all();
    ESP_LOGI(TAG, "Updating %s, %d bytes", partition->label, (int)req->content_len);

    esp_ota_handle_t ota = 0;
    esp_err_t err;
    if (is_spiffs) {
        esp_vfs_spiffs_unregister(NULL);
        err = esp_partition_erase_range(partition, 0, partition->size);
    } else {
        err = esp_ota_begin(partition, OTA_SIZE_UNKNOWN, &ota);
    }

    size_t received = 0;
    int timeouts = 0;
    while (err == ESP_OK && received < req->content_len) {
        size_t left = req->content_len - received;
        int ret = httpd_req_recv(req, buf, left < 4096 ? left : 4096);
        if (ret == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 6) continue;
        if (ret <= 0) {
            err = ESP_ERR_TIMEOUT;
            break;
        }
        timeouts = 0;
        err = is_spiffs ? esp_partition_write(partition, received, buf, ret) : esp_ota_write(ota, buf, ret);
        received += ret;
    }
    free(buf);

    if (!is_spiffs && ota) {
        if (err == ESP_OK) {
            err = esp_ota_end(ota);
            if (err == ESP_OK) err = esp_ota_set_boot_partition(partition);
        } else {
            esp_ota_abort(ota);
        }
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Update failed after %d bytes (%s)", (int)received, esp_err_to_name(err));
        return fail(req, HTTPD_500, is_spiffs ? "The update failed. Upload the web pages again."
                                              : "The update failed. The old firmware is still in place.");
    }

    httpd_resp_sendstr(req, "Update installed. Restarting.");
    vTaskDelay(pdMS_TO_TICKS(2000));
    esp_restart();
    return ESP_OK;
}

// --- Web pages. The build gzips them, so they go out exactly as stored. ---

static esp_err_t recovery_handler(httpd_req_t *req) {
    httpd_resp_set_type(req, "text/html");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, RECOVERY_PAGE);
}

static esp_err_t send_file(httpd_req_t *req, const char *path, const char *type) {
    struct stat st;
    FILE *f = stat(path, &st) == 0 ? fopen(path, "r") : NULL;
    if (!f) return ESP_ERR_NOT_FOUND;
    char *data = malloc(st.st_size);
    bool ok = data && fread(data, 1, st.st_size, f) == st.st_size;
    fclose(f);
    if (!ok) {
        free(data);
        return fail(req, HTTPD_500, "Couldn't read the page");
    }

    // The page names its CSS and JS by content (app.js?v=1a2b3c4d), so those can be
    // kept for good. The page itself is always fetched, which is how changes are noticed.
    char version[12];
    httpd_resp_set_hdr(req, "Cache-Control", query_value(req, "v", version, sizeof(version))
        ? "public, max-age=31536000, immutable" : "no-cache");
    httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
    httpd_resp_set_type(req, type);
    esp_err_t err = httpd_resp_send(req, data, st.st_size);
    free(data);
    return err;
}

static esp_err_t index_handler(httpd_req_t *req) {
    esp_err_t err = send_file(req, "/spiffs/index.html.gz", "text/html");
    return err == ESP_ERR_NOT_FOUND ? recovery_handler(req) : err;
}

static esp_err_t asset_handler(httpd_req_t *req) {
    bool js = strncmp(req->uri, "/app.js", 7) == 0;
    esp_err_t err = send_file(req, js ? "/spiffs/app.js.gz" : "/spiffs/style.css.gz", js ? "text/javascript" : "text/css");
    return err == ESP_ERR_NOT_FOUND ? httpd_resp_send_404(req) : err;
}

// --- Routes ---

typedef struct {
    const char *uri;
    httpd_method_t method;
    esp_err_t (*handler)(httpd_req_t *req);
    bool is_public;
} route_t;

static const route_t routes[] = {
    {"/",                    HTTP_GET,  index_handler,         true},
    {"/app.js",              HTTP_GET,  asset_handler,         true},
    {"/style.css",           HTTP_GET,  asset_handler,         true},
    {"/recovery",            HTTP_GET,  recovery_handler,      true},
    {"/api/login",           HTTP_POST, login_handler,         true},
    {"/api/logout",          HTTP_POST, logout_handler,        false},
    {"/api/status",          HTTP_GET,  status_handler,        false},
    {"/api/relay",           HTTP_GET,  relay_handler,         false},
    {"/api/routine/control", HTTP_GET,  run_handler,           false},
    {"/api/routines",        HTTP_GET,  routines_get_handler,  false},
    {"/api/routines",        HTTP_POST, routines_save_handler, false},
    {"/api/ota",             HTTP_POST, ota_handler,           false},
};
#define NUM_ROUTES (sizeof(routes) / sizeof(routes[0]))

static esp_err_t dispatch(httpd_req_t *req) {
    const route_t *route = req->user_ctx;
    if (route->method == HTTP_POST && !from_our_page(req)) return fail(req, "403 Forbidden", "Missing X-Autowater header");
    if (!route->is_public && !auth_is_signed_in(req)) {
        httpd_resp_set_status(req, "401 Unauthorized");
        httpd_resp_set_type(req, "application/json");
        httpd_resp_set_hdr(req, "Cache-Control", "no-store");
        httpd_resp_sendstr(req, auth_needs_setup() ? "{\"setup\":true}" : "{\"setup\":false}");
        return req->content_len ? ESP_FAIL : ESP_OK;
    }
    return route->handler(req);
}

esp_err_t web_server_start(void) {
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.max_uri_handlers = NUM_ROUTES;
    config.stack_size = 8192;
    config.lru_purge_enable = true; // Drop the oldest idle browser rather than refuse a new one

    auth_init();
    httpd_handle_t server = NULL;
    esp_err_t err = httpd_start(&server, &config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to start the web server (%s)", esp_err_to_name(err));
        return err;
    }
    for (int i = 0; i < NUM_ROUTES; i++) {
        httpd_uri_t uri = {
            .uri = routes[i].uri,
            .method = routes[i].method,
            .handler = dispatch,
            .user_ctx = (void *)&routes[i]
        };
        ESP_ERROR_CHECK(httpd_register_uri_handler(server, &uri));
    }
    ESP_LOGI(TAG, "Web server started");
    return ESP_OK;
}
