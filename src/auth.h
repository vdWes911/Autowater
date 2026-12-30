#pragma once
#include <stdbool.h>
#include "esp_http_server.h"

#define AUTH_MIN_PASSWORD 8

typedef enum {
    AUTH_OK = 0,
    AUTH_WRONG_PASSWORD,
    AUTH_TOO_SHORT,     // Only when choosing the first password
    AUTH_TOO_MANY_TRIES,
    AUTH_ERROR
} auth_result_t;

void auth_init(void);

// True until someone has chosen a password
bool auth_needs_setup(void);

// Does this request carry a valid session cookie?
bool auth_is_signed_in(httpd_req_t *req);

// Checks the password, or sets it if there is none yet. On AUTH_OK, writes the
// Set-Cookie value into cookie, which must outlive the response.
auth_result_t auth_sign_in(const char *password, bool remember, char *cookie, size_t cookie_size);

// Forgets this browser, or every browser
esp_err_t auth_sign_out(httpd_req_t *req, bool everywhere);
