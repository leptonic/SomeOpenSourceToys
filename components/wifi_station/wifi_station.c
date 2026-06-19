/**
 * wifi_station.c
 *
 * Connects to a WiFi AP using ESP-IDF v5.x WiFi STA API (event-driven).
 * On successful IP assignment, starts NTP (SNTP) time sync.
 * After NTP sync, calls UserApp_OnNtpSynced() to update the RTC.
 */

#include <string.h>
#include <time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "esp_netif_sntp.h"

#include "wifi_station.h"
#include "user_app.h"

static const char *TAG = "WiFiSTA";

#define WIFI_SSID      "L_L"
#define WIFI_PASSWORD  "ainiyiwannian@"
#define WIFI_MAX_RETRY  8

#define NTP_SERVER_0   "pool.ntp.org"
#define NTP_SERVER_1   "cn.ntp.org.cn"
#define NTP_SYNC_TIMEOUT_SEC  60

static int  s_retry_num = 0;
static bool s_ntp_synced = false;

// ─── SNTP sync notification callback ────────────────────────────────────────
static void sntp_notify_cb(struct timeval *tv) {
    ESP_LOGI(TAG, "NTP sync callback triggered");
    s_ntp_synced = true;
}

// ─── Wait for NTP sync, then write RTC (runs in dedicated task) ─────────
static void ntp_wait_task(void *arg) {
    int retry = 0;
    while (!s_ntp_synced && retry < NTP_SYNC_TIMEOUT_SEC) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        retry++;
        if (retry % 5 == 0) {
            time_t now = {0};
            struct tm timeinfo = {0};
            time(&now);
            localtime_r(&now, &timeinfo);
            ESP_LOGI(TAG, "Waiting NTP sync... (%d/%ds) time=%04d/%02d/%02d %02d:%02d:%02d",
                     retry, NTP_SYNC_TIMEOUT_SEC,
                     timeinfo.tm_year + 1900, timeinfo.tm_mon + 1,
                     timeinfo.tm_mday, timeinfo.tm_hour,
                     timeinfo.tm_min, timeinfo.tm_sec);
        }
    }
    if (s_ntp_synced) {
        ESP_LOGI(TAG, "NTP time sync complete — writing RTC");
        UserApp_OnNtpSynced();
    } else {
        ESP_LOGW(TAG, "NTP time sync timeout — using RTC time");
    }
    vTaskDelete(NULL);
}

// ─── Start SNTP after WiFi gets IP ─────────────────────────────────────────
static void start_sntp(void) {
    ESP_LOGI(TAG, "Initializing SNTP: %s", NTP_SERVER_0);

    // Set timezone to China (UTC+8)
    setenv("TZ", "CST-8", 1);
    tzset();

    // Use simple single-server SNTP config (v5.4.3 macro)
    esp_sntp_config_t sntp_cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG(NTP_SERVER_0);
    sntp_cfg.smooth_sync   = true;
    sntp_cfg.sync_cb       = sntp_notify_cb;
    sntp_cfg.wait_for_sync = false;   // non-blocking
    sntp_cfg.start         = true;

    esp_err_t err = esp_netif_sntp_init(&sntp_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "SNTP init failed: %s", esp_err_to_name(err));
        return;
    }

    ESP_LOGI(TAG, "SNTP init OK, waiting for sync...");

    // Wait for sync in a separate task (non-blocking to main WiFi task)
    xTaskCreatePinnedToCore(ntp_wait_task, "ntpWait", 4 * 1024,
                             NULL, 2, NULL, 0);
}

// ─── WiFi event handler ─────────────────────────────────────────────────────
static void wifi_event_handler(void *arg, esp_event_base_t event_base,
                              int32_t event_id, void *event_data) {
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        if (s_retry_num < WIFI_MAX_RETRY) {
            esp_wifi_connect();
            s_retry_num++;
            ESP_LOGW(TAG, "Retry WiFi (%d/%d)", s_retry_num, WIFI_MAX_RETRY);
        } else {
            ESP_LOGE(TAG, "WiFi connect failed after %d retries", WIFI_MAX_RETRY);
        }
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
        char ip_str[16] = {0};
        snprintf(ip_str, sizeof(ip_str), "%d.%d.%d.%d",
                 IP2STR(&event->ip_info.ip));
        ESP_LOGI(TAG, "Got IP: %s", ip_str);
        s_retry_num = 0;
        UserApp_SetWifiStatus(ip_str);

        // Start NTP sync now that we have internet
        start_sntp();
    }
}

// ─── Public API ────────────────────────────────────────────────────────────
void WifiStation_Start(void) {
    // Initialize NVS (needed for WiFi config storage)
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES ||
        ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        ret = nvs_flash_init();
    }

    // Initialize TCP/IP stack
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    // WiFi config
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                             &wifi_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                             &wifi_event_handler, NULL));

    wifi_config_t wifi_config = {
        .sta = {
            .ssid = WIFI_SSID,
            .password = WIFI_PASSWORD,
            .threshold.authmode = WIFI_AUTH_WPA2_PSK,
            .pmf_cfg = {
                .capable = true,
                .required = false
            },
        },
    };
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
    ESP_ERROR_CHECK(esp_wifi_start());

    ESP_LOGI(TAG, "Connecting to WiFi SSID:%s", WIFI_SSID);
    esp_wifi_connect();
}
