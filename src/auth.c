#include "auth.h"
#include "esp_log.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mbedtls/constant_time.h"
#include "mbedtls/pkcs5.h"
#include "mbedtls/sha256.h"
#include "nvs.h"
#include <stdio.h>
#include <string.h>

#define AUTH_NAMESPACE "auth"
#define HASH_SIZE 32
#define TOKEN_CHARS (HASH_SIZE * 2)
#define MAX_SESSIONS 6
#define PASSWORD_ROUNDS 5000
#define TRIES_BEFORE_PAUSE 5
#define PAUSE_MS 30000
#define YEAR_SEC 31536000

static const char *TAG = "AUTH";

// Only hashes are stored, never the password or the cookies themselves
typedef struct {
    uint8_t salt[16];
    uint8_t hash[HASH_SIZE];
} password_t;

typedef struct {
    uint8_t count;
    uint8_t hash[MAX_SESSIONS][HASH_SIZE]; // Oldest first
} sessions_t;

// The web server handles one request at a time, so these need no lock
static bool has_password;
static bool storage_failed;
static password_t password_saved;
static sessions_t sessions;
static int failed_tries;
static TickType_t paused_until;

static esp_err_t save(const char *key, const void *data, size_t size) {
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(AUTH_NAMESPACE, NVS_READWRITE, &nvs);
    if (err != ESP_OK) return err;
    err = nvs_set_blob(nvs, key, data, size);
    if (err == ESP_OK) err = nvs_commit(nvs);
    nvs_close(nvs);
    if (err != ESP_OK) ESP_LOGE(TAG, "Saving %s failed (%s)", key, esp_err_to_name(err));
    return err;
}

void auth_init(void) {
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(AUTH_NAMESPACE, NVS_READONLY, &nvs);
    if (err == ESP_ERR_NVS_NOT_FOUND) return; // Nothing saved yet
    if (err == ESP_OK) {
        size_t size = sizeof(password_saved);
        err = nvs_get_blob(nvs, "password", &password_saved, &size);
        has_password = err == ESP_OK && size == sizeof(password_saved);
        size = sizeof(sessions);
        if (nvs_get_blob(nvs, "sessions", &sessions, &size) != ESP_OK || size != sizeof(sessions) ||
            sessions.count > MAX_SESSIONS) {
            memset(&sessions, 0, sizeof(sessions));
        }
        nvs_close(nvs);
    }
    // An unreadable password must not let the next visitor choose a new one
    storage_failed = !has_password && err != ESP_ERR_NVS_NOT_FOUND;
    if (storage_failed) ESP_LOGE(TAG, "Can't read the password (%s)", esp_err_to_name(err));
}

bool auth_needs_setup(void) {
    return !has_password && !storage_failed;
}

static bool hash_password(const char *password, const uint8_t *salt, uint8_t *out) {
    return mbedtls_pkcs5_pbkdf2_hmac_ext(MBEDTLS_MD_SHA256, (const uint8_t *)password, strlen(password),
                                         salt, sizeof(password_saved.salt), PASSWORD_ROUNDS, HASH_SIZE, out) == 0;
}

// Index of the session this request's cookie belongs to, or -1
static int find_session(httpd_req_t *req) {
    char token[TOKEN_CHARS + 1];
    size_t size = sizeof(token);
    if (httpd_req_get_cookie_val(req, "session", token, &size) != ESP_OK || strlen(token) != TOKEN_CHARS) return -1;

    uint8_t hash[HASH_SIZE];
    if (mbedtls_sha256((const uint8_t *)token, TOKEN_CHARS, hash, 0) != 0) return -1;
    for (int i = 0; i < sessions.count; i++) {
        if (mbedtls_ct_memcmp(hash, sessions.hash[i], HASH_SIZE) == 0) return i;
    }
    return -1;
}

bool auth_is_signed_in(httpd_req_t *req) {
    return find_session(req) >= 0;
}

static void remove_session(sessions_t *s, int i) {
    memmove(s->hash[i], s->hash[i + 1], (s->count - i - 1) * HASH_SIZE);
    s->count--;
}

auth_result_t auth_sign_in(const char *password, bool remember, char *cookie, size_t cookie_size) {
    if (storage_failed) return AUTH_ERROR;
    if (failed_tries >= TRIES_BEFORE_PAUSE) {
        if ((int32_t)(xTaskGetTickCount() - paused_until) < 0) return AUTH_TOO_MANY_TRIES;
        failed_tries = 0;
    }

    if (has_password) {
        uint8_t hash[HASH_SIZE];
        if (!hash_password(password, password_saved.salt, hash)) return AUTH_ERROR;
        if (mbedtls_ct_memcmp(hash, password_saved.hash, HASH_SIZE) != 0) {
            if (++failed_tries >= TRIES_BEFORE_PAUSE) paused_until = xTaskGetTickCount() + pdMS_TO_TICKS(PAUSE_MS);
            return AUTH_WRONG_PASSWORD;
        }
        failed_tries = 0;
    } else {
        if (strlen(password) < AUTH_MIN_PASSWORD) return AUTH_TOO_SHORT;
        password_t fresh;
        esp_fill_random(fresh.salt, sizeof(fresh.salt));
        if (!hash_password(password, fresh.salt, fresh.hash) ||
            save("password", &fresh, sizeof(fresh)) != ESP_OK) return AUTH_ERROR;
        password_saved = fresh;
        has_password = true;
    }

    uint8_t random[HASH_SIZE];
    char token[TOKEN_CHARS + 1];
    esp_fill_random(random, sizeof(random));
    for (int i = 0; i < HASH_SIZE; i++) sprintf(&token[i * 2], "%02x", random[i]);

    sessions_t updated = sessions;
    if (updated.count == MAX_SESSIONS) remove_session(&updated, 0);
    if (mbedtls_sha256((const uint8_t *)token, TOKEN_CHARS, updated.hash[updated.count], 0) != 0) return AUTH_ERROR;
    updated.count++;
    if (save("sessions", &updated, sizeof(updated)) != ESP_OK) return AUTH_ERROR;
    sessions = updated;

    // Without Max-Age the browser drops the cookie when it closes
    int n = snprintf(cookie, cookie_size, "session=%s; Path=/; HttpOnly; SameSite=Strict", token);
    if (remember) snprintf(cookie + n, cookie_size - n, "; Max-Age=%d", YEAR_SEC);
    return AUTH_OK;
}

esp_err_t auth_sign_out(httpd_req_t *req, bool everywhere) {
    sessions_t updated = sessions;
    if (everywhere) {
        memset(&updated, 0, sizeof(updated));
    } else {
        int i = find_session(req);
        if (i < 0) return ESP_OK;
        remove_session(&updated, i);
    }
    esp_err_t err = save("sessions", &updated, sizeof(updated));
    if (err == ESP_OK) sessions = updated;
    return err;
}
