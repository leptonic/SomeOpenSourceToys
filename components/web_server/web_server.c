#include <string.h>
#include <ctype.h>
#include <stdlib.h>
#include "esp_log.h"
#include "esp_http_server.h"

#include "web_server.h"
#include "user_app.h"

static const char *TAG = "WebSrv";

#define WEB_PASSWORD "clocktemp"

/*
 * HTML page served at GET /
 * Concatenated C string — adjacent literals are merged by the compiler.
 */
static const char *INDEX_HTML =
    "<!DOCTYPE html>"
    "<html><head>"
    "<meta charset=\"UTF-8\">"
    "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
    "<title>ClockTemp</title>"
    "<style>"
      "body{font-family:sans-serif;background:#f0f0f0;margin:20px;text-align:center}"
      ".box{max-width:420px;margin:20px auto;background:#fff;padding:20px;border-radius:10px;box-shadow:0 2px 8px rgba(0,0,0,0.1)}"
      "h2{margin:0 0 14px 0;color:#333}"
      "label{display:block;text-align:left;font-weight:bold;margin-top:10px;color:#555}"
      "input[type=password],input[type=text]{"
        "width:100%;padding:8px;margin-top:4px;box-sizing:border-box;"
        "border:1px solid #ccc;border-radius:5px;font-size:15px}"
      "button{"
        "width:100%;padding:10px;margin-top:16px;border:none;border-radius:5px;"
        "background:#4CAF50;color:#fff;font-size:16px;cursor:pointer}"
      "button:hover{background:#45a049}"
      "#status{margin-top:12px;font-size:14px}"
    "</style>"
    "</head><body>"
    "<div class=\"box\">"
    "<h2>ClockTemp Text Setup</h2>"
    "<label>Password</label>"
    "<input type=\"password\" id=\"pw\" placeholder=\"Enter password\">"
    "<label>Line 1</label>"
    "<input type=\"text\" id=\"l1\" maxlength=\"30\">"
    "<label>Line 2</label>"
    "<input type=\"text\" id=\"l2\" maxlength=\"30\">"
    "<label>Line 3</label>"
    "<input type=\"text\" id=\"l3\" maxlength=\"30\">"
    "<label>Line 4</label>"
    "<input type=\"text\" id=\"l4\" maxlength=\"30\">"
    "<label>Gyro Threshold (m/s²)</label>"
    "<input type=\"number\" id=\"thr\" min=\"0.1\" max=\"20.0\" step=\"0.1\" value=\"2.0\">"
    "<button onclick=\"doUpdate()\">Refresh</button>"
    "<p id=\"status\"></p>"
    "</div>"
    "<script>"
    "function doUpdate(){"
      "var pw=document.getElementById('pw').value;"
      "var thr=document.getElementById('thr').value;"
      "var params='pw='+encodeURIComponent(pw)"
        "+'&l1='+encodeURIComponent(document.getElementById('l1').value)"
        "+'&l2='+encodeURIComponent(document.getElementById('l2').value)"
        "+'&l3='+encodeURIComponent(document.getElementById('l3').value)"
        "+'&l4='+encodeURIComponent(document.getElementById('l4').value)"
        "+'&thr='+encodeURIComponent(thr);"
      "var s=document.getElementById('status');"
      "s.innerText='Sending...';"
      "fetch('/update',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:params})"
        ".then(function(r){"
          "if(r.status===200) s.innerText='OK!';"
          "else if(r.status===403) s.innerText='Wrong password';"
          "else s.innerText='Error '+r.status;"
        "})"
        ".catch(function(){s.innerText='Network error';});"
    "}"
    "</script>"
    "</body></html>";

/* ── URL-decode a %XX-encoded string ─────────────────────────────── */
static void url_decode(const char *src, char *dst, size_t dstsz) {
    size_t o = 0;
    for (size_t i = 0; src[i] && o < dstsz - 1; ) {
        if (src[i] == '%' && src[i+1] && src[i+2] &&
            isxdigit((unsigned char)src[i+1]) && isxdigit((unsigned char)src[i+2])) {
            unsigned char h = src[i+1];
            unsigned char l = src[i+2];
            unsigned char c = (h <= '9' ? (h - '0') * 16 : (tolower(h) - 'a' + 10) * 16)
                            + (l <= '9' ? (l - '0') : (tolower(l) - 'a' + 10));
            dst[o++] = (char)c;
            i += 3;
        } else if (src[i] == '+') {
            dst[o++] = ' ';
            i++;
        } else {
            dst[o++] = src[i++];
        }
    }
    dst[o] = '\0';
}

/* ── Extract a form field value from a URL-encoded body ────────────── */
static void get_form_value(const char *body, const char *key,
                          char *buf, size_t bufsz) {
    buf[0] = '\0';
    char look[32];
    int klen = snprintf(look, sizeof(look), "%s=", key);
    const char *p = strstr(body, look);
    if (!p) return;
    p += klen;
    const char *end = strchr(p, '&');
    int vlen = end ? (int)(end - p) : (int)strlen(p);
    if (vlen > (int)bufsz - 1) vlen = (int)bufsz - 1;
    char tmp[128];
    memcpy(tmp, p, vlen);
    tmp[vlen] = '\0';
    url_decode(tmp, buf, bufsz);
}

/* ── GET / → serve HTML ──────────────────────────────────────────── */
static esp_err_t index_handler(httpd_req_t *req) {
    httpd_resp_set_type(req, "text/html; charset=UTF-8");
    httpd_resp_send(req, INDEX_HTML, HTTPD_RESP_USE_STRLEN);
    return ESP_OK;
}

/* ── POST /update → parse form, update display ──────────────────── */
static esp_err_t update_handler(httpd_req_t *req) {
    char buf[512];
    int len = req->content_len;
    if (len > (int)sizeof(buf) - 1) len = (int)sizeof(buf) - 1;
    if (len <= 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Bad request");
        return ESP_OK;
    }
    int r = httpd_req_recv(req, buf, len);
    if (r <= 0) return ESP_FAIL;
    buf[r] = '\0';

    /* check password */
    char pw[64];
    get_form_value(buf, "pw", pw, sizeof(pw));
    if (strcmp(pw, WEB_PASSWORD) != 0) {
        httpd_resp_set_status(req, "403 Forbidden");
        httpd_resp_send(req, "Wrong password", 16);
        return ESP_OK;
    }

    /* extract 4 lines */
    char l1[128] = {0}, l2[128] = {0}, l3[128] = {0}, l4[128] = {0};
    get_form_value(buf, "l1", l1, sizeof(l1));
    get_form_value(buf, "l2", l2, sizeof(l2));
    get_form_value(buf, "l3", l3, sizeof(l3));
    get_form_value(buf, "l4", l4, sizeof(l4));

    ESP_LOGI(TAG, "Updating lines: '%s' | '%s' | '%s' | '%s'",
              l1, l2, l3, l4);

    UserApp_SetLines(
        l1[0] ? l1 : NULL,
        l2[0] ? l2 : NULL,
        l3[0] ? l3 : NULL,
        l4[0] ? l4 : NULL
    );

    /* parse gyro threshold */
    char thr[32] = {0};
    get_form_value(buf, "thr", thr, sizeof(thr));
    if (thr[0]) {
        float thr_val = atof(thr);
        UserApp_SetGyroThreshold(thr_val);
    }

    httpd_resp_send(req, "OK", 2);
    return ESP_OK;
}

/* ── Start HTTP server ───────────────────────────────────────────── */
void WebServer_Start(void) {
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.server_port = 80;

    httpd_handle_t server = NULL;
    if (httpd_start(&server, &config) != ESP_OK) {
        ESP_LOGE(TAG, "Failed to start HTTP server");
        return;
    }

    httpd_uri_t uri_get = {
        .uri      = "/",
        .method   = HTTP_GET,
        .handler  = index_handler,
        .user_ctx = NULL
    };
    httpd_register_uri_handler(server, &uri_get);

    httpd_uri_t uri_post = {
        .uri      = "/update",
        .method   = HTTP_POST,
        .handler  = update_handler,
        .user_ctx = NULL
    };
    httpd_register_uri_handler(server, &uri_post);

    ESP_LOGI(TAG, "HTTP server started on port 80");
}
